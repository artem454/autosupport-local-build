#include "AutoSupportsSubsystem.h"

#include "EngineUtils.h"
#include "Engine/World.h"
#include "Components/SplineComponent.h"
#include "Patching/NativeHookManager.h"
#include "FGBuildableSubsystem.h"
#include "FGLightweightBuildableSubsystem.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "Resources/FGBuildingDescriptor.h"
#include "Buildables/FGBuildable.h"
#include "Buildables/FGBuildableFoundation.h"
#include "Buildables/FGBuildableWalkway.h"
#include "Buildables/FGBuildableRailroadTrack.h"
#include "Hologram/FGFoundationHologram.h"
#include "Hologram/FGRailroadTrackHologram.h"
#include "Hologram/FGWalkwayHologram.h"
#include "Hologram/FGBuildableHologram.h"
#include "Hologram/FGHologram.h"
#include "Tests/FGTestBlueprintFunctionLibrary.h"
#include "FGBuildableBeam.h"
#include "Equipment/FGBuildGun.h"
#include "Equipment/FGBuildGunBuild.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "FGRailroadTrackConnectionComponent.h"
#include "FGDismantleInterface.h"
#include "AutoSupportsSettings.h"
#include "FGCharacterPlayer.h"
#include "FGInventoryComponent.h"
#include "FGCentralStorageSubsystem.h"
#include "InstanceData.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace
{
	FString ShortName(const UClass* Class)
	{
		FString N = Class ? Class->GetName() : FString();
		N.RemoveFromStart(TEXT("Build_"));
		N.RemoveFromEnd(TEXT("_C"));
		return N;
	}
	bool IsSupportPiece(const UClass* C)
	{
		const FString N = ShortName(C);
		return N.Contains(TEXT("Pillar")) || N == TEXT("Beam");
	}
	bool IsGroundName(const FString& W)
	{
		return W.Contains(TEXT("Landscape")) || W.Contains(TEXT("Cliff")) || W.Contains(TEXT("StaticMeshActor")) || W.Contains(TEXT("Rock")) || W.Contains(TEXT("NodeMesh"));
	}
	// what gets supports, and how far its underside is below its origin
	bool SupportKind(UClass* C, float& OutBottom)
	{
		if (!C || ShortName(C).Contains(TEXT("Pillar"))) return false;
		if (C->IsChildOf(AFGBuildableFoundation::StaticClass())) { OutBottom = GetDefault<AFGBuildableFoundation>(C)->mHeight * 0.5f; return true; }
		if (C->IsChildOf(AFGBuildableWalkway::StaticClass())) { OutBottom = 30.f; return true; }
		return false;
	}
}

DEFINE_LOG_CATEGORY_STATIC(LogAutoSupports, Log, All);

// ---------- build gun lift (hooks are global; settings come from the live subsystem) ----------
namespace AutoSupportsLift
{
	static bool bOn = true;
	static double Height = 300.0;
	// free placement: aimed at nothing (the sky over a valley...), the build gun gets a point anyway: where the aim
	// meets the height of the last thing built, or FreeDistance ahead
	static bool bFree = true;
	static double FreeDistance = 3000.0;
	static double LastZ = TNumericLimits<double>::Lowest();
	static bool bSynthetic = false;
	// what the supports shown under the current hologram cost (already the share); charged with the hologram,
	// and what was charged that way is credit the supports are then paid from
	static TArray<FItemAmount> PreviewCost;
	static TMap<TSubclassOf<UFGItemDescriptor>, int32> Prepaid;
	static int32 Depth = 0;           // the same function may be hooked through more than one class
	static bool IsOurs(const AActor* Holo) { return Holo && (Holo->IsA<AFGFoundationHologram>() || Holo->IsA<AFGRailroadTrackHologram>() || Holo->IsA<AFGWalkwayHologram>()); }
	static FHitResult Lifted(const FHitResult& Hit)
	{
		if (!bOn || !Hit.bBlockingHit || bSynthetic) return Hit;
		const AActor* A = Hit.GetActor();
		if (A && (A->IsA<AFGBuildable>() || !IsGroundName(A->GetClass()->GetName()))) return Hit;
		FHitResult H = Hit;
		H.Location.Z += Height;
		H.ImpactPoint.Z += Height;
		return H;
	}
	static void Install()
	{
		static bool bDone = false;
		if (bDone) return;
		bDone = true;
		SUBSCRIBE_METHOD_VIRTUAL(AFGFoundationHologram::SetHologramLocationAndRotation, GetMutableDefault<AFGFoundationHologram>(),
			[](auto& Scope, AFGFoundationHologram* Self, const FHitResult& Hit) { Scope(Self, Lifted(Hit)); });
		SUBSCRIBE_METHOD_VIRTUAL(AFGRailroadTrackHologram::SetHologramLocationAndRotation, GetMutableDefault<AFGRailroadTrackHologram>(),
			[](auto& Scope, AFGRailroadTrackHologram* Self, const FHitResult& Hit) { Scope(Self, Lifted(Hit)); });
		SUBSCRIBE_METHOD_VIRTUAL(AFGBuildableHologram::SetHologramLocationAndRotation, GetMutableDefault<AFGWalkwayHologram>(),
			[](auto& Scope, AFGBuildableHologram* Self, const FHitResult& Hit) { Scope(Self, Self && Self->IsA<AFGWalkwayHologram>() ? Lifted(Hit) : Hit); });
		// aimed at nothing: make up the point
		SUBSCRIBE_METHOD_AFTER(AFGBuildGun::TraceForBuilding, [](const AFGBuildGun* Gun, APawn* Pawn, FHitResult& Hit)
		{
			bSynthetic = false;
			if (!bFree || Hit.bBlockingHit || !Gun || !Pawn) return;
			const UFGBuildGunStateBuild* State = Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState());
			if (!State || !IsOurs(State->GetHologram())) return;
			const APlayerController* PC = Cast<APlayerController>(Pawn->GetController());
			if (!PC) return;
			FVector Eye; FRotator View;
			PC->GetPlayerViewPoint(Eye, View);
			const FVector Dir = View.Vector();
			FVector P = Eye + Dir * FreeDistance;
			if (LastZ > TNumericLimits<double>::Lowest() && Dir.Z < -0.03)
			{
				const double T = (LastZ - Eye.Z) / Dir.Z;
				if (T > 300.0 && T < 20000.0) P = Eye + Dir * T;
			}
			Hit.bBlockingHit = true;
			Hit.Location = Hit.ImpactPoint = P;
			Hit.Normal = Hit.ImpactNormal = FVector::UpVector;
			Hit.TraceStart = Eye;
			Hit.TraceEnd = P;
			Hit.Distance = FVector::Dist(Eye, P);
			bSynthetic = true;
		});
		// the hologram's cost takes in its supports
		auto Cost = [](auto& Scope, const AFGHologram* Self, bool bChildren)
		{
			if (Depth > 0 || !IsOurs(Self) || PreviewCost.IsEmpty()) return;
			++Depth;
			TArray<FItemAmount> R = Scope(Self, bChildren);
			--Depth;
			for (const FItemAmount& A : PreviewCost)
			{
				FItemAmount* Same = R.FindByPredicate([&](const FItemAmount& B) { return B.ItemClass == A.ItemClass; });
				if (Same) Same->Amount += A.Amount; else R.Add(A);
			}
			Scope.Override(R);
		};
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::GetCost, GetMutableDefault<AFGRailroadTrackHologram>(), Cost);
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::GetCost, GetMutableDefault<AFGFoundationHologram>(), Cost);
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::GetCost, GetMutableDefault<AFGWalkwayHologram>(), Cost);
		// built: what it cost for its supports is theirs
		auto Built = [](auto& Scope, AFGHologram* Self, TArray<AActor*>& Children, FNetConstructionID Id)
		{
			if (Depth > 0 || !IsOurs(Self)) return;
			const TArray<FItemAmount> Paid = PreviewCost;
			++Depth;
			AActor* R = Scope(Self, Children, Id);
			--Depth;
			if (R) for (const FItemAmount& A : Paid) Prepaid.FindOrAdd(A.ItemClass) += A.Amount;
			Scope.Override(R);
		};
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::Construct, GetMutableDefault<AFGRailroadTrackHologram>(), Built);
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::Construct, GetMutableDefault<AFGFoundationHologram>(), Built);
		SUBSCRIBE_METHOD_VIRTUAL(AFGHologram::Construct, GetMutableDefault<AFGWalkwayHologram>(), Built);
		// and let the hologram take a point with nothing under it
		SUBSCRIBE_METHOD_VIRTUAL(AFGBuildableHologram::IsValidHitResult, GetMutableDefault<AFGFoundationHologram>(),
			[](auto& Scope, const AFGBuildableHologram* Self, const FHitResult& Hit)
			{
				if (bSynthetic && IsOurs(Self)) Scope.Override(true);
			});
	}
}

void UAutoSupportsBeamStrategy::PreSpawnBuildable(AFGBuildable* buildable)
{
	Super::PreSpawnBuildable(buildable);
	if (AFGBuildableBeam* Beam = Cast<AFGBuildableBeam>(buildable)) Beam->SetLength(Length);
}

void UAutoSupportsTrackStrategy::PreSpawnBuildable(AFGBuildable* buildable)
{
	buildable->Tags.AddUnique(FName(TEXT("AutoSupports")));
	Super::PreSpawnBuildable(buildable);
	AFGBuildableRailroadTrack* Track = Cast<AFGBuildableRailroadTrack>(buildable);
	if (!Track) return;
	const FTransform& T = Track->GetActorTransform();
	TArray<FSplinePointData>& Data = *Track->GetMutableSplinePointData();
	Data.Reset();
	for (int32 i = 0; i < Points.Num(); ++i) Data.Emplace(T.InverseTransformPosition(Points[i]), T.InverseTransformVector(Arrive[i]), T.InverseTransformVector(Leave[i]));
	for (int32 End = 0; End < 2; ++End)
		if (UFGRailroadTrackConnectionComponent* Mine = Track->GetConnection(End))
			for (UFGRailroadTrackConnectionComponent* Other : End == 0 ? Join0 : Join1) if (Other) Mine->AddConnection(Other);
}

UFGRailroadTrackConnectionComponent* UAutoSupportsSubsystem::SetNeighbourEnd(UFGRailroadTrackConnectionComponent* Comp, double NewZ)
{
	AFGBuildableRailroadTrack* N = Comp ? Cast<AFGBuildableRailroadTrack>(Comp->GetOwner()) : nullptr;
	if (!N || ShortName(N->GetClass()).Contains(TEXT("Integrated"))) return nullptr;
	TArray<FSplinePointData>* Data = N->GetMutableSplinePointData();
	if (!Data || Data->Num() < 2) return nullptr;
	const int32 End = N->GetConnection(0) == Comp ? 0 : 1, Last = Data->Num() - 1, Other = 1 - End;
	UFGRailroadTrackConnectionComponent* OtherC = N->GetConnection(Other);
	const FTransform T = N->GetActorTransform();
	UAutoSupportsTrackStrategy* S = NewObject<UAutoSupportsTrackStrategy>(this);
	for (int32 i = 0; i <= Last; ++i)
	{
		FVector P = T.TransformPosition((*Data)[i].Location);
		if ((End == 0 && i == 0) || (End == 1 && i == Last)) P.Z = NewZ;
		FVector A = T.TransformVector((*Data)[i].ArriveTangent), Lv = T.TransformVector((*Data)[i].LeaveTangent);
		A.Z = 0; Lv.Z = 0;
		S->Points.Add(P); S->Arrive.Add(A); S->Leave.Add(Lv);
	}
	// the raised end is joined from the re-laid new track; the other end keeps its neighbours
	if (OtherC) (Other == 0 ? S->Join0 : S->Join1) = OtherC->GetConnections();
	S->mBuiltWithRecipe = N->GetBuiltWithRecipe();
	S->mPlayBuildEffect = false;
	UClass* Class = N->GetClass();
	ClearSupportsAlong(N, true);
	IFGDismantleInterface::Execute_Dismantle(N);
	AFGBuildableRailroadTrack* New = Cast<AFGBuildableRailroadTrack>(UFGTestBlueprintFunctionLibrary::SpawnBuildableFromClass(Class, T, GetWorld(), S));
	return New ? New->GetConnection(End) : nullptr;
}

// Takes support pieces away along a track: bOwn = the ones carrying it (everything under its line, it is being re-laid),
// otherwise the ones standing in its way (a block inside the train's space): the whole stack at that spot goes.
void UAutoSupportsSubsystem::ClearSupportsAlong(AFGBuildableRailroadTrack* Track, bool bOwn)
{
	USplineComponent* Spline = Track ? Track->GetSplineComponent() : nullptr;
	AFGLightweightBuildableSubsystem* LW = AFGLightweightBuildableSubsystem::Get(GetWorld());
	if (!Spline || !LW) return;
	const FBox Box = Track->GetComponentsBoundingBox().ExpandBy(FVector(400.0, 400.0, 200000.0));
	struct FPiece { TSubclassOf<AFGBuildable> Class; int32 Index; FVector At; };
	TArray<FPiece> Pieces;
	for (const auto& Pair : LW->GetAllLightweightBuildableInstances())
	{
		if (!IsSupportPiece(Pair.Key)) continue;
		for (int32 i = 0; i < Pair.Value.Num(); ++i)
			if (Pair.Value[i].IsValid() && Box.IsInside(Pair.Value[i].Transform.GetLocation())) Pieces.Add({ Pair.Key, i, Pair.Value[i].Transform.GetLocation() });
	}
	TArray<AFGBuildable*> Actors;
	for (TActorIterator<AFGBuildable> It(GetWorld()); It; ++It)
		if (IsSupportPiece(It->GetClass()) && Box.IsInside(It->GetActorLocation())) Actors.Add(*It);
	if (Pieces.IsEmpty() && Actors.IsEmpty()) return;
	// spots (x, y) whose stack goes
	TArray<FVector2D> Spots;
	const float L = Spline->GetSplineLength();
	auto Check = [&](const FVector& At)
	{
		const FVector Q = Spline->FindLocationClosestToWorldLocation(At, ESplineCoordinateSpace::World);
		if (FVector::Dist2D(At, Q) > 350.0) return;
		const bool bHit = bOwn ? At.Z < Q.Z : (At.Z + 200.0 > Q.Z - 50.0 && At.Z - 200.0 < Q.Z + 550.0);
		if (bHit) Spots.AddUnique(FVector2D(FMath::RoundToDouble(At.X / 25.0) * 25.0, FMath::RoundToDouble(At.Y / 25.0) * 25.0));
	};
	for (const FPiece& P : Pieces) Check(P.At);
	for (AFGBuildable* A : Actors) Check(A->GetActorLocation());
	if (Spots.IsEmpty()) return;
	auto OnSpot = [&](const FVector& At) { for (const FVector2D& S : Spots) if (FVector2D::Distance(S, FVector2D(At.X, At.Y)) < 60.0) return true; return false; };
	// a piece below another track that passes under this one belongs to that track: it stays
	TArray<USplineComponent*> Lower;
	if (bOwn)
		for (TActorIterator<AFGBuildableRailroadTrack> It(GetWorld()); It; ++It)
			if (*It != Track && It->GetSplineComponent() && Box.Intersect(It->GetComponentsBoundingBox())) Lower.Add(It->GetSplineComponent());
	auto UnderAnother = [&](const FVector& At, double OurZ)
	{
		for (USplineComponent* O : Lower)
		{
			const FVector Q = O->FindLocationClosestToWorldLocation(At, ESplineCoordinateSpace::World);
			if (FVector::Dist2D(At, Q) < 400.0 && Q.Z < OurZ - 100.0 && At.Z < Q.Z) return true;
		}
		return false;
	};
	for (const FPiece& P : Pieces)
	{
		if (!OnSpot(P.At)) continue;
		const FVector Q = Spline->FindLocationClosestToWorldLocation(P.At, ESplineCoordinateSpace::World);
		if (bOwn && UnderAnother(P.At, Q.Z)) continue;
		LW->RemoveByInstanceIndex(P.Class, P.Index);
	}
	for (AFGBuildable* A : Actors) if (OnSpot(A->GetActorLocation())) IFGDismantleInterface::Execute_Dismantle(A);
}

bool UAutoSupportsSubsystem::LiftTrack(AFGBuildableRailroadTrack* Track)
{
	TArray<FSplinePointData>* Data = Track->GetMutableSplinePointData();
	USplineComponent* Spline = Track->GetSplineComponent();
	if (!Data || Data->Num() < 2 || !Spline) return false;
	const FTransform T = Track->GetActorTransform();
	const int32 Last = Data->Num() - 1;
	UFGRailroadTrackConnectionComponent* C0 = Track->GetConnection(0);
	UFGRailroadTrackConnectionComponent* C1 = Track->GetConnection(1);
	TArray<UFGRailroadTrackConnectionComponent*> N0 = C0 ? C0->GetConnections() : TArray<UFGRailroadTrackConnectionComponent*>();
	TArray<UFGRailroadTrackConnectionComponent*> N1 = C1 ? C1->GetConnections() : TArray<UFGRailroadTrackConnectionComponent*>();
	// an end can move if it is free, or joined to one plain track whose end meets only this one (that track is re-laid with it);
	// an end at a switch never moves
	const bool bFree0 = N0.Num() == 0, bFree1 = N1.Num() == 0;
	const bool bMove0 = bFree0 || (N0.Num() == 1 && N0[0] && N0[0]->GetConnections().Num() == 1);
	const bool bMove1 = bFree1 || (N1.Num() == 1 && N1[0] && N1[0]->GetConnections().Num() == 1);
	const FVector E0 = T.TransformPosition((*Data)[0].Location), E1 = T.TransformPosition((*Data)[Last].Location);
	const double Run = FMath::Max(100.0, FVector::Dist2D(E0, E1));
	const float L = Spline->GetSplineLength();
	auto Ground = [&](const FVector& P) { double G; return GroundBelow(P + FVector(0, 0, 50), 100.0, G, Track) == 0 ? G : TNumericLimits<double>::Lowest(); };

	// 1. free ends come up LiftHeight over the ground
	double D0 = 0, D1 = 0;
	if (bFree0 && LiftHeight > 0) { const double G = Ground(E0); if (G > TNumericLimits<double>::Lowest() && E0.Z < G + LiftHeight) D0 = G + LiftHeight - E0.Z; }
	if (bFree1 && LiftHeight > 0) { const double G = Ground(E1); if (G > TNumericLimits<double>::Lowest() && E1.Z < G + LiftHeight) D1 = G + LiftHeight - E1.Z; }

	// 2. crossings: another track within 5 m sideways at a real angle and closer than CrossClearance in height.
	//    This one (the new one) goes CrossClearance over it if it is level or higher, under it if lower (and the ground lets it)
	TSet<const AActor*> Skip;
	Skip.Add(Track);
	for (UFGRailroadTrackConnectionComponent* C : N0) if (C) Skip.Add(C->GetOwner());
	for (UFGRailroadTrackConnectionComponent* C : N1) if (C) Skip.Add(C->GetOwner());
	auto MeetsHere = [&](AFGBuildableRailroadTrack* O)
	{
		for (int32 k = 0; k < 2; ++k)
			if (UFGRailroadTrackConnectionComponent* OC = O->GetConnection(k))
				if (FVector::Dist(OC->GetConnectorLocation(), E0) < 300.0 || FVector::Dist(OC->GetConnectorLocation(), E1) < 300.0) return true;
		return false;
	};
	const FBox Mine = Track->GetComponentsBoundingBox().ExpandBy(1500.0);
	TArray<USplineComponent*> Others;
	for (TActorIterator<AFGBuildableRailroadTrack> It(GetWorld()); It; ++It)
		if (!Skip.Contains(*It) && It->GetSplineComponent() && Mine.Intersect(It->GetComponentsBoundingBox()) && !MeetsHere(*It)) Others.Add(It->GetSplineComponent());
	double Need = 0, NeedF = 0.5;               // the biggest change asked for (signed) and where along the piece
	for (float D = 0.f; D <= L && Others.Num(); D += 200.f)
	{
		const double F = L > 0 ? D / L : 0.5;
		const FVector P0 = Spline->GetLocationAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);
		const double Pz = P0.Z + D0 * (1 - F) + D1 * F;                 // with the ground lift already in
		const FVector Dir = Spline->GetDirectionAtDistanceAlongSpline(D, ESplineCoordinateSpace::World).GetSafeNormal2D();
		for (USplineComponent* O : Others)
		{
			const float Key = O->FindInputKeyClosestToWorldLocation(P0);
			const FVector Q = O->GetLocationAtSplineInputKey(Key, ESplineCoordinateSpace::World);
			if (FVector::Dist2D(P0, Q) > 500.0 || FMath::Abs(Q.Z - Pz) >= CrossClearance) continue;
			const FVector OD = O->GetDirectionAtSplineInputKey(Key, ESplineCoordinateSpace::World).GetSafeNormal2D();
			if (FMath::Abs(FVector::DotProduct(Dir, OD)) > 0.94) continue;         // alongside, not across
			double Want = Q.Z + CrossClearance - Pz;                               // over it
			if (Pz < Q.Z - 100.0)
			{
				// lower than it: under it, unless the ground is in the way
				const double Under = Q.Z - CrossClearance - Pz;
				const double G = Ground(FVector(P0.X, P0.Y, Q.Z - CrossClearance));
				if (G == TNumericLimits<double>::Lowest() || Q.Z - CrossClearance > G + 100.0) Want = Under;
			}
			if (FMath::Abs(Want) > FMath::Abs(Need)) { Need = Want; NeedF = F; }
		}
	}

	// 3. how the ends move to give that change: the whole piece if both ends can, else the free end, else with the neighbour
	auto Grade = [&](double a, double b) { return FMath::Abs((E1.Z + b) - (E0.Z + a)) / Run; };
	if (FMath::Abs(Need) > 1.0)
	{
		struct FOpt { double A, B; };
		TArray<FOpt> Opts;
		if (bFree0 && bFree1) Opts.Add({ D0 + Need, D1 + Need });
		if (bFree1 && NeedF > 0.15) Opts.Add({ D0, D1 + Need / NeedF });
		if (bFree0 && NeedF < 0.85) Opts.Add({ D0 + Need / (1 - NeedF), D1 });
		if (bMove0 && bMove1) Opts.Add({ D0 + Need, D1 + Need });
		if (bMove1 && NeedF > 0.15) Opts.Add({ D0, D1 + Need / NeedF });
		if (bMove0 && NeedF < 0.85) Opts.Add({ D0 + Need / (1 - NeedF), D1 });
		bool bDone = false;
		for (const FOpt& O : Opts) if (Grade(O.A, O.B) <= 0.12) { D0 = O.A; D1 = O.B; bDone = true; break; }
		if (!bDone && Grade(D0, D1) > 0.12) { D0 = D1 = 0; }
	}
	else if (Grade(D0, D1) > 0.12) { D0 = D1 = 0; }
	if (FMath::Abs(D0) < 10.0 && FMath::Abs(D1) < 10.0) return false;

	// 4. re-lay: neighbours first (their shared end moves), then this one joined to them
	UAutoSupportsTrackStrategy* Strategy = NewObject<UAutoSupportsTrackStrategy>(this);
	for (int32 i = 0; i <= Last; ++i)
	{
		FVector P = T.TransformPosition((*Data)[i].Location);
		if (i == 0) P.Z += D0;
		if (i == Last) P.Z += D1;
		FVector A = T.TransformVector((*Data)[i].ArriveTangent), Lv = T.TransformVector((*Data)[i].LeaveTangent);
		A.Z = 0; Lv.Z = 0;                    // level tangents: moved ends do not dive
		Strategy->Points.Add(P); Strategy->Arrive.Add(A); Strategy->Leave.Add(Lv);
	}
	Strategy->Join0 = N0;
	Strategy->Join1 = N1;
	if (N0.Num() == 1 && FMath::Abs(D0) >= 10.0)
	{
		if (UFGRailroadTrackConnectionComponent* R = SetNeighbourEnd(N0[0], Strategy->Points[0].Z)) Strategy->Join0 = { R };
		else Strategy->Points[0].Z = E0.Z;
	}
	if (N1.Num() == 1 && FMath::Abs(D1) >= 10.0)
	{
		if (UFGRailroadTrackConnectionComponent* R = SetNeighbourEnd(N1[0], Strategy->Points[Last].Z)) Strategy->Join1 = { R };
		else Strategy->Points[Last].Z = E1.Z;
	}
	Strategy->mBuiltWithRecipe = Track->GetBuiltWithRecipe();
	Strategy->mPlayBuildEffect = false;
	UClass* Class = Track->GetClass();
	ClearSupportsAlong(Track, true);
	IFGDismantleInterface::Execute_Dismantle(Track);
	return UFGTestBlueprintFunctionLibrary::SpawnBuildableFromClass(Class, T, GetWorld(), Strategy) != nullptr;
}

bool UAutoSupportsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE) && World->GetNetMode() != NM_Client;
}

void UAutoSupportsSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (!AFGBuildableSubsystem::Get(&InWorld)) return;       // the main menu
	AutoSupportsLift::bOn = bLift;
	AutoSupportsLift::Height = LiftHeight;
	AutoSupportsLift::bFree = bFreePlacement;
	AutoSupportsLift::FreeDistance = FreeDistance;
	AutoSupportsLift::Install();
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float Dt)
	{
		Clock += Dt;
		PreviewClock += Dt;
		if (Clock >= 2.0f) { Clock = 0.f; Scan(); }
		if (PreviewClock >= 0.1f) { PreviewClock = 0.f; UpdatePreview(); }
		return true;
	}));
	UE_LOG(LogAutoSupports, Warning, TEXT("AutoSupports: on (lift %.0f cm, supports from %.0f cm)"), LiftHeight, MinSupportHeight);
}

void UAutoSupportsSubsystem::Deinitialize()
{
	if (Ticker.IsValid()) { FTSTicker::GetCoreTicker().RemoveTicker(Ticker); Ticker.Reset(); }
	AutoSupportsLift::PreviewCost.Reset();
	AutoSupportsLift::Prepaid.Reset();
	Super::Deinitialize();
}

bool UAutoSupportsSubsystem::FindRecipe(const FString& Name, TSubclassOf<UFGRecipe>& OutRecipe, TSubclassOf<AFGBuildable>& OutClass)
{
	if (const auto* Hit = RecipeCache.Find(Name)) { OutRecipe = Hit->Key; OutClass = Hit->Value; return OutClass != nullptr; }
	AFGRecipeManager* Recipes = AFGRecipeManager::Get(GetWorld());
	if (!Recipes) return false;
	for (TSubclassOf<UFGRecipe> Recipe : Recipes->GetAllAvailableRecipes())
		for (const FItemAmount& Product : UFGRecipe::GetProducts(Recipe))
		{
			TSubclassOf<UFGBuildingDescriptor> Descriptor(Product.ItemClass);
			if (!Descriptor) continue;
			TSubclassOf<AFGBuildable> Class = UFGBuildingDescriptor::GetBuildableClass(Descriptor);
			if (Class && ShortName(Class).Equals(Name, ESearchCase::IgnoreCase))
			{
				RecipeCache.Add(Name, { Recipe, Class });
				OutRecipe = Recipe; OutClass = Class;
				return true;
			}
		}
	RecipeCache.Add(Name, { nullptr, nullptr });
	return false;
}

void UAutoSupportsSubsystem::Place(const TCHAR* Name, const FVector& At, double Yaw)
{
	TSubclassOf<UFGRecipe> Recipe;
	TSubclassOf<AFGBuildable> Class;
	if (!FindRecipe(Name, Recipe, Class)) return;
	if (bPlanning) { Planned.Add({ Class, Recipe, FTransform(FRotator(0.0, Yaw, 0.0), At), 0.0 }); return; }
	UAutoSupportsSpawnStrategy* Strategy = NewObject<UAutoSupportsSpawnStrategy>(this);
	Strategy->mBuiltWithRecipe = Recipe;
	Strategy->mPlayBuildEffect = false;
	UFGTestBlueprintFunctionLibrary::SpawnBuildableFromClass(Class, FTransform(FRotator(0.0, Yaw, 0.0), At), GetWorld(), Strategy);
	Placed.Add(FVector2D(At.X, At.Y));
}

int32 UAutoSupportsSubsystem::GroundBelow(const FVector& From, double CarriedGap, double& OutZ, const AActor* Ignore) const
{
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams Params(TEXT("AutoSupportsGround"), true);
	if (Ignore) Params.AddIgnoredActor(Ignore);
	const AActor* Lightweight = AFGLightweightBuildableSubsystem::Get(GetWorld());
	FVector A = From;
	double Water = TNumericLimits<double>::Lowest();
	for (int32 i = 0; i < 24; ++i)
	{
		FHitResult Hit;
		if (!GetWorld()->LineTraceSingleByObjectType(Hit, A, From - FVector(0, 0, 200000), Objects, Params)) break;
		AActor* Actor = Hit.GetActor();
		const FString What = Actor ? Actor->GetClass()->GetName() : FString();
		const bool bBuilt = Actor && (Actor->IsA<AFGBuildable>() || Actor == Lightweight || What.Contains(TEXT("AbstractInstanceManager")));
		if (bBuilt) return 1;          // carried already, or something built below a stem would go through
		if (!bBuilt && (What.Contains(TEXT("Water")) || What.Contains(TEXT("River"))) && Water == TNumericLimits<double>::Lowest()) Water = Hit.ImpactPoint.Z - 300.0;
		if (!bBuilt && IsGroundName(What)) { OutZ = FMath::Max<double>(Hit.ImpactPoint.Z, Water); return 0; }
		A = Hit.ImpactPoint - FVector(0, 0, 30);
		if (Actor) Params.AddIgnoredActor(Actor);
	}
	if (Water > TNumericLimits<double>::Lowest()) { OutZ = Water; return 0; }
	return -1;
}

bool UAutoSupportsSubsystem::BuildSupport(const FVector& Top, double Yaw, double Ground, bool bCrossbar, const AActor* Own)
{
	// Top: underside of what is carried. PillarMiddle_Concrete is a 4 m block with its pivot in the middle.
	// The blocks are planned first; if any would stand in a train's way on any track (its own rails excepted), none is built.
	struct FBlock { const TCHAR* Name; FVector At; bool bBar; };
	TArray<FBlock> Plan;
	const FVector Across = FRotator(0, Yaw + 90.0, 0).Vector();
	double Z = Top.Z - 200.0;
	if (bCrossbar)
	{
		for (const double Off : { -200.0, 200.0 }) Plan.Add({ TEXT("PillarMiddle_Concrete"), FVector(Top.X, Top.Y, Z) + Across * Off, true });
		Z -= 400.0;
	}
	const double Gap = Z + 200.0 - Ground;                 // from the stem's top down to the ground
	if (Gap >= 800.0)
	{
		// tall: a footing on the ground, the stem down onto it
		Plan.Add({ TEXT("PillarBase"), FVector(Top.X, Top.Y, Ground + 150.0), false });
		for (; Z + 200.0 > Ground + 350.0; Z -= 400.0) Plan.Add({ TEXT("PillarMiddle_Concrete"), FVector(Top.X, Top.Y, Z), false });
	}
	else if (Gap >= 100.0)
	{
		// low: just the stem, its last block sunk into the ground (blocks are 4 m)
		for (; Z + 200.0 > Ground; Z -= 400.0) Plan.Add({ TEXT("PillarMiddle_Concrete"), FVector(Top.X, Top.Y, Z), false });
	}
	if (Plan.IsEmpty()) return false;
	FBox Box(ForceInit);
	for (const FBlock& B : Plan) Box += B.At;
	Box = Box.ExpandBy(800.0);
	for (TActorIterator<AFGBuildableRailroadTrack> It(GetWorld()); It; ++It)
	{
		USplineComponent* S = It->GetSplineComponent();
		if (!S || !Box.Intersect(It->GetComponentsBoundingBox())) continue;
		for (const FBlock& B : Plan)
		{
			if (*It == Own && B.bBar) continue;                  // the crossbar sits right under its own rails
			const FVector Q = S->FindLocationClosestToWorldLocation(B.At, ESplineCoordinateSpace::World);
			const double Side = (*It == Own) ? 250.0 : 450.0;   // a block is 4 m wide, a track bed about 5 m
			if (FVector::Dist2D(B.At, Q) < Side && B.At.Z + 200.0 > Q.Z - 50.0 && B.At.Z - 200.0 < Q.Z + 600.0) return false;
		}
	}
	TArray<TPair<TSubclassOf<UFGRecipe>, int32>> Bill;
	for (const FBlock& B : Plan)
	{
		TSubclassOf<UFGRecipe> R; TSubclassOf<AFGBuildable> C;
		if (FindRecipe(B.Name, R, C)) Bill.Add({ R, 1 });
	}
	if (!Pay(Bill)) return false;
	for (const FBlock& B : Plan) Place(B.Name, B.At, Yaw);
	return true;
}

// A track along a cliff edge: a console of steel beams out of the cliff face beside it, instead of a tall column.
// The face is looked for sideways under the rails; a level beam from inside the rock to past the far rail carries the
// track, a 45 degree brace from lower on the face holds the beam. Only where the face is there for both.
bool UAutoSupportsSubsystem::BuildCliffBracket(const FVector& Top, const FVector& Dir, double Ground, const AActor* Own)
{
	if (!bCliffBrackets) return false;
	TSubclassOf<UFGRecipe> Recipe;
	TSubclassOf<AFGBuildable> Class;
	if (!FindRecipe(TEXT("Beam"), Recipe, Class)) return false;
	const AFGBuildableBeam* Def = GetDefault<AFGBuildableBeam>(Class);
	const double Size = Def->GetSize() > 0 ? Def->GetSize() : 50.0;
	const double MaxLen = Def->GetMaxLength() > 0 ? Def->GetMaxLength() : 4800.0;
	const FVector Fwd = Dir.GetSafeNormal2D();
	const FVector Side = FVector(-Fwd.Y, Fwd.X, 0.0);
	const double BeamZ = Top.Z - Size * 0.5;                     // its top right under the track bed (rail - 20)
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams Params(TEXT("AutoSupportsCliff"), true);
	if (Own) Params.AddIgnoredActor(Own);
	// the face: the closest rock/landscape sideways (either side), nothing built in between
	auto Face = [&](const FVector& From, const FVector& Way, double& OutDist)
	{
		FHitResult Hit;
		if (!GetWorld()->LineTraceSingleByObjectType(Hit, From, From + Way * CliffReach, Objects, Params)) return false;
		const AActor* A = Hit.GetActor();
		if (!A || A->IsA<AFGBuildable>() || !IsGroundName(A->GetClass()->GetName())) return false;
		OutDist = Hit.Distance;
		return true;
	};
	double Best = TNumericLimits<double>::Max();
	FVector Out = FVector::ZeroVector;
	for (const double S : { 1.0, -1.0 })
	{
		double D;
		if (Face(FVector(Top.X, Top.Y, BeamZ), Side * S, D) && D >= 250.0 && D < Best) { Best = D; Out = Side * S; }
	}
	if (Best == TNumericLimits<double>::Max()) return false;
	// level beam: from 1 m inside the rock to 2.5 m past the middle of the track (the far rail and a bit)
	const FVector In = Out;                                        // towards the rock
	const FVector Start = FVector(Top.X, Top.Y, BeamZ) + In * (Best + 100.0);
	const double Len = Best + 100.0 + 250.0;
	if (Len > MaxLen) return false;
	// brace: 45 degrees from the face, Drop under the beam, to the beam Drop out from the face
	const double Drop = FMath::Clamp(Best * 0.8, 200.0, FMath::Min(800.0, Top.Z - Ground - 200.0));
	if (Drop < 200.0) return false;
	double DB;
	if (!Face(FVector(Top.X, Top.Y, BeamZ - Drop), In, DB) || DB > Best + 300.0) return false;     // the face goes on down there
	const FVector BraceStart = FVector(Top.X, Top.Y, BeamZ - Drop) + In * (DB + 50.0);
	const FVector BraceEnd = FVector(Top.X, Top.Y, BeamZ - Size * 0.5) + In * FMath::Max(0.0, Best - Drop);
	const FVector BraceDir = BraceEnd - BraceStart;
	// nothing in a train's way on another track
	for (TActorIterator<AFGBuildableRailroadTrack> It(GetWorld()); It; ++It)
	{
		if (*It == Own) continue;
		USplineComponent* S = It->GetSplineComponent();
		if (!S || !It->GetComponentsBoundingBox().ExpandBy(Len + 500.0).IsInside(Top)) continue;
		for (double F = 0.0; F <= 1.0; F += 0.1)
			for (const FVector& At : { Start - In * Len * F, BraceStart + BraceDir * F })
			{
				const FVector Q = S->FindLocationClosestToWorldLocation(At, ESplineCoordinateSpace::World);
				if (FVector::Dist2D(At, Q) < 300.0 && At.Z > Q.Z - 100.0 && At.Z < Q.Z + 600.0) return false;
			}
	}
	auto Spawn = [&](const FVector& From, const FVector& Way, double Length)
	{
		if (bPlanning) { Planned.Add({ Class, Recipe, FTransform(Way.Rotation(), From), Length }); return; }
		UAutoSupportsBeamStrategy* Strategy = NewObject<UAutoSupportsBeamStrategy>(this);
		Strategy->mBuiltWithRecipe = Recipe;
		Strategy->mPlayBuildEffect = false;
		Strategy->Length = Length;
		UFGTestBlueprintFunctionLibrary::SpawnBuildableFromClass(Class, FTransform(Way.Rotation(), From), GetWorld(), Strategy);
	};
	if (!Pay({ { Recipe, Def->GetDismantleReturnsMultiplierForBeam(Len) }, { Recipe, Def->GetDismantleReturnsMultiplierForBeam(BraceDir.Size()) } })) return false;
	Spawn(Start, -In, Len);
	Spawn(BraceStart, BraceDir.GetSafeNormal(), BraceDir.Size());
	Placed.Add(FVector2D(Top.X, Top.Y));
	return true;
}

// The supports' share of the cost (Mods menu: free, 25, 50, 75, 100 %) from the player's inventory, then the
// dimensional storage; with not enough of something nothing is taken and the support is not built.
bool UAutoSupportsSubsystem::Pay(const TArray<TPair<TSubclassOf<UFGRecipe>, int32>>& Bill)
{
	const double Share = UAutoSupportsSettings::CostShare(this);
	if (Share <= 0.0) return true;
	if (bPlanning) { PlanBill.Append(Bill); return true; }
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	AFGCharacterPlayer* Player = PC ? Cast<AFGCharacterPlayer>(PC->GetPawn()) : nullptr;
	UFGInventoryComponent* Inventory = Player ? Player->GetInventory() : nullptr;
	if (!Inventory) return false;
	if (Inventory->GetNoBuildCost()) { AutoSupportsLift::Prepaid.Reset(); return true; }   // the game's own "no build cost" covers them too
	TMap<TSubclassOf<UFGItemDescriptor>, double> Sum;
	for (const auto& Line : Bill)
		for (const FItemAmount& Item : UFGRecipe::GetIngredients(GetWorld(), Line.Key))
			Sum.FindOrAdd(Item.ItemClass) += Item.Amount * Line.Value * Share;
	AFGCentralStorageSubsystem* Storage = AFGCentralStorageSubsystem::Get(GetWorld());
	TMap<TSubclassOf<UFGItemDescriptor>, int32> Need;
	for (const auto& It : Sum)
	{
		int32 N = FMath::CeilToInt(It.Value - 1e-6);
		if (int32* Credit = AutoSupportsLift::Prepaid.Find(It.Key))
		{
			const int32 Use = FMath::Min(*Credit, N);          // paid with the hologram
			*Credit -= Use;
			N -= Use;
		}
		if (N <= 0) continue;
		if (Inventory->GetNumItems(It.Key) + (Storage ? Storage->GetNumItemsFromCentralStorage(It.Key) : 0) < N) return false;
		Need.Add(It.Key, N);
	}
	for (const auto& It : Need)
	{
		const int32 FromInventory = FMath::Min(It.Value, Inventory->GetNumItems(It.Key));
		if (FromInventory > 0) Inventory->Remove(It.Key, FromInventory);
		if (It.Value > FromInventory && Storage) Storage->TryRemoveItemsFromCentralStorage(It.Key, It.Value - FromInventory);
	}
	return true;
}

bool UAutoSupportsSubsystem::SupportNear(const FVector& At, double Radius) const
{
	for (const FVector2D& P : Placed) if (FVector2D::Distance(P, FVector2D(At.X, At.Y)) < Radius) return true;
	if (AFGLightweightBuildableSubsystem* LW = AFGLightweightBuildableSubsystem::Get(GetWorld()))
		for (const auto& Pair : LW->GetAllLightweightBuildableInstances())
		{
			if (!IsSupportPiece(Pair.Key)) continue;
			for (const FRuntimeBuildableInstanceData& I : Pair.Value)
				if (I.IsValid() && I.Transform.GetLocation().Z < At.Z && FVector2D::Distance(FVector2D(I.Transform.GetLocation()), FVector2D(At.X, At.Y)) < Radius) return true;
		}
	return false;
}

void UAutoSupportsSubsystem::Scan()
{
	if (!GetWorld()) return;
	AutoSupportsLift::bOn = bLift;
	AutoSupportsLift::Height = LiftHeight;
	TArray<TPair<FVector, double>> Foundations;          // underside middle, yaw
	TArray<AFGBuildableRailroadTrack*> Tracks;
	// railway tracks (actors): new since the last look; not a station's own track, not laid by a tool (tagged)
	for (TActorIterator<AFGBuildableRailroadTrack> It(GetWorld()); It; ++It)
	{
		if (ShortName(It->GetClass()).Contains(TEXT("Integrated"))) continue;
		if (KnownTracks.Contains(It->GetFName())) continue;
		KnownTracks.Add(It->GetFName());
		if (bPrimed && bEnabled && !It->Tags.Contains(FName(TEXT("ClaudeBridge"))))
		{
			if (!It->Tags.Contains(FName(TEXT("AutoSupports"))) && bLift && LiftTrack(*It)) continue;   // the re-laid one comes next time
			Tracks.Add(*It);
			if (USplineComponent* Sp = It->GetSplineComponent()) AutoSupportsLift::LastZ = Sp->GetLocationAtDistanceAlongSpline(Sp->GetSplineLength(), ESplineCoordinateSpace::World).Z;
		}
	}
	// foundations, ramps, walkways that are actors (freshly built ones are; they turn lightweight later)
	for (TActorIterator<AFGBuildable> It(GetWorld()); It; ++It)
	{
		float Bottom = 0.f;
		if (!SupportKind(It->GetClass(), Bottom)) continue;
		if (KnownTracks.Contains(It->GetFName())) continue;
		KnownTracks.Add(It->GetFName());
		if (bPrimed && bEnabled)
		{
			Foundations.Add({ It->GetActorLocation() - FVector(0, 0, Bottom), It->GetActorRotation().Yaw });
			AutoSupportsLift::LastZ = It->GetActorLocation().Z - Bottom;     // free placement goes on at this level
		}
	}
	// foundations, ramps, walkways (lightweight instances): slots that became valid since the last look
	if (AFGLightweightBuildableSubsystem* LW = AFGLightweightBuildableSubsystem::Get(GetWorld()))
		for (const auto& Pair : LW->GetAllLightweightBuildableInstances())
		{
			float Bottom = 0.f;
			if (!SupportKind(Pair.Key, Bottom)) continue;
			TBitArray<>& Seen = SeenInstances.FindOrAdd(Pair.Key);
			if (Seen.Num() < Pair.Value.Num()) Seen.Add(false, Pair.Value.Num() - Seen.Num());
			for (int32 i = 0; i < Pair.Value.Num(); ++i)
			{
				const bool bValid = Pair.Value[i].IsValid();
				if (bValid && !Seen[i] && bPrimed && bEnabled)
					Foundations.Add({ Pair.Value[i].Transform.GetLocation() - FVector(0, 0, Bottom), Pair.Value[i].Transform.Rotator().Yaw });
				Seen[i] = bValid;
			}
		}
	bPrimed = true;            // what stood there when the world loaded is left alone
	if (Tracks.IsEmpty() && Foundations.IsEmpty()) return;
	Placed.Reset();
	int32 Built = 0;
	for (const auto& F : Foundations) Built += SupportFoundation(F.Key, F.Value, nullptr);
	for (AFGBuildableRailroadTrack* T : Tracks)
	{
		USplineComponent* Spline = T->GetSplineComponent();
		if (!Spline) continue;
		ClearSupportsAlong(T, false);       // nothing may stand in the train's way
		Built += SupportTrack(Spline, T);
	}
	if (Built) UE_LOG(LogAutoSupports, Warning, TEXT("AutoSupports: %d supports (%d tracks, %d foundations)"), Built, Tracks.Num(), Foundations.Num());
}

int32 UAutoSupportsSubsystem::SupportFoundation(const FVector& Top, double Yaw, const AActor* Own)
{
	if (SupportNear(Top, FoundationSpacing)) return 0;
	double G;
	if (GroundBelow(Top - FVector(0, 0, 20), 300.0, G, Own) != 0 || Top.Z - G < MinSupportHeight) return 0;
	return BuildSupport(Top, Yaw, G, false, nullptr) ? 1 : 0;
}

int32 UAutoSupportsSubsystem::SupportTrack(USplineComponent* Spline, const AActor* T)
{
	int32 Built = 0;
	{
		const float L = Spline->GetSplineLength();
		TArray<float> At;
		if (L < TrackSpacing) At.Add(L * 0.5f); else for (float D = TrackSpacing * 0.5f; D < L - 600.f; D += TrackSpacing) At.Add(D);
		for (const float D : At)
		{
			const FVector P = Spline->GetLocationAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);
			const FVector Dir = Spline->GetDirectionAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);
			const FVector Top = P - FVector(0, 0, 20);
			if (SupportNear(Top, 600.0)) continue;
			bool bTight = false;
			for (TActorIterator<AFGBuildableRailroadTrack> O(GetWorld()); O && !bTight; ++O)
			{
				if (*O == T || !O->GetSplineComponent() || !O->GetComponentsBoundingBox().ExpandBy(800.0).IsInside(P)) continue;
				const FVector Q = O->GetSplineComponent()->FindLocationClosestToWorldLocation(P, ESplineCoordinateSpace::World);
				bTight = FVector::Dist2D(P, Q) < 600.0 && FMath::Abs(Q.Z - P.Z) < 800.0;
			}
			if (bTight) continue;
			double G;
			const int32 Under = GroundBelow(Top - FVector(0, 0, 100), 600.0, G, T);
			if (Under == 1) continue;
			const bool bDeep = Under == -1 || Top.Z - G >= CliffDrop;
			if (bDeep && BuildCliffBracket(Top, Dir, Under == 0 ? G : Top.Z - 100000.0, T)) { ++Built; continue; }
			if (Under != 0 || Top.Z - G < MinSupportHeight) continue;
			if (BuildSupport(Top, Dir.Rotation().Yaw, G, true, T)) ++Built;
		}
	}
	return Built;
}

// ---------- preview: the supports the current hologram would get, drawn in the hologram's look, cost on its bill ----------
void UAutoSupportsSubsystem::UpdatePreview()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const AFGCharacterPlayer* Player = PC ? Cast<AFGCharacterPlayer>(PC->GetPawn()) : nullptr;
	const AFGBuildGun* Gun = Player ? Player->GetBuildGun() : nullptr;
	const UFGBuildGunStateBuild* State = Gun ? Cast<UFGBuildGunStateBuild>(Gun->GetCurrentState()) : nullptr;
	AFGHologram* Holo = State ? State->GetHologram() : nullptr;
	Planned.Reset();
	PlanBill.Reset();
	if (bEnabled && Holo && AutoSupportsLift::IsOurs(Holo) && !Holo->IsHidden())
	{
		const TArray<FVector2D> Kept = Placed;
		Placed.Reset();
		bPlanning = true;
		if (Holo->IsA<AFGRailroadTrackHologram>())
		{
			if (USplineComponent* Spline = Holo->FindComponentByClass<USplineComponent>())
				if (Spline->GetSplineLength() > 100.f) SupportTrack(Spline, Holo);
		}
		else
		{
			float Bottom = 0.f;
			if (SupportKind(Holo->GetBuildClass(), Bottom))
				SupportFoundation(Holo->GetActorLocation() - FVector(0, 0, Bottom), Holo->GetActorRotation().Yaw, Holo);
		}
		bPlanning = false;
		Placed = Kept;
	}
	// the bill, as the share of the full cost
	TMap<TSubclassOf<UFGItemDescriptor>, double> Sum;
	const double Share = UAutoSupportsSettings::CostShare(this);
	for (const auto& Line : PlanBill)
		for (const FItemAmount& Item : UFGRecipe::GetIngredients(GetWorld(), Line.Key))
			Sum.FindOrAdd(Item.ItemClass) += Item.Amount * Line.Value * Share;
	AutoSupportsLift::PreviewCost.Reset();
	for (const auto& It : Sum)
		if (const int32 N = FMath::CeilToInt(It.Value - 1e-6)) AutoSupportsLift::PreviewCost.Add(FItemAmount(It.Key, N));

	// shown as the game's own holograms of those pieces (blue like the one in the build gun), never built
	APawn* Owner = PC ? PC->GetPawn() : nullptr;
	int32 Used = 0;
	for (const FPlanned& Piece : Planned)
	{
		if (!Owner || !Piece.Recipe) continue;
		if (Used == PreviewHolos.Num() || !IsValid(PreviewHolos[Used]) || PreviewRecipes[Used] != Piece.Recipe)
		{
			if (Used < PreviewHolos.Num() && IsValid(PreviewHolos[Used])) PreviewHolos[Used]->Destroy();
			AFGHologram* H = AFGHologram::SpawnHologramFromRecipe(Piece.Recipe, Owner, Piece.Where.GetLocation(), Owner);
			if (!H) continue;
			H->SetActorTickEnabled(false);          // nothing of the build gun's placement logic runs on it
			H->SetActorEnableCollision(false);
			if (Used == PreviewHolos.Num()) { PreviewHolos.Add(H); PreviewRecipes.Add(Piece.Recipe); }
			else { PreviewHolos[Used] = H; PreviewRecipes[Used] = Piece.Recipe; }
		}
		AFGHologram* H = PreviewHolos[Used++];
		H->SetActorLocationAndRotation(Piece.Where.GetLocation(), Piece.Where.GetRotation());
		FVector Scale(1.0);
		if (Piece.Length > 0.0)
		{
			// a beam: its default length stretched to this one
			const AFGBuildableBeam* Beam = Cast<AFGBuildableBeam>(Piece.Class.GetDefaultObject());
			const double Default = Beam && Beam->GetDefaultLength() > 0 ? Beam->GetDefaultLength() : 400.0;
			Scale.X = Piece.Length / Default;
		}
		H->SetActorScale3D(Scale);
		H->SetPlacementMaterialState(Holo ? Holo->GetHologramMaterialState() : EHologramMaterialState::HMS_OK);
		H->SetActorHiddenInGame(false);
	}
	for (int32 i = Used; i < PreviewHolos.Num(); ++i) if (IsValid(PreviewHolos[i])) PreviewHolos[i]->SetActorHiddenInGame(true);
	static int32 LastPieces = -1, LastShown = -1;
	if (Planned.Num() != LastPieces || Used != LastShown)
	{
		LastPieces = Planned.Num(); LastShown = Used;
		UE_LOG(LogAutoSupports, Warning, TEXT("AutoSupports preview: %d pieces, %d holograms"), Planned.Num(), Used);
	}
}
