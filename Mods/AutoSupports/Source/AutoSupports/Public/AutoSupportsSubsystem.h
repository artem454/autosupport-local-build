#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Containers/Ticker.h"
#include "Tests/FGBuildableSpawnStrategy_Factory.h"
#include "AutoSupportsSubsystem.generated.h"

class AFGBuildable;
class UFGRecipe;

/** Spawns any buildable (pillars included) the way the build gun would, without a build effect. */
UCLASS()
class AUTOSUPPORTS_API UAutoSupportsSpawnStrategy : public UFGBuildableSpawnStrategy_Factory
{
	GENERATED_BODY()
public:
	virtual bool IsCompatibleWith(AFGBuildable* buildable) const override { return true; }
};

/** Spawns a beam of a given length. */
UCLASS()
class AUTOSUPPORTS_API UAutoSupportsBeamStrategy : public UAutoSupportsSpawnStrategy
{
	GENERATED_BODY()
public:
	virtual void PreSpawnBuildable(AFGBuildable* buildable) override;
	float Length = 400.f;
};

/** Re-lays a railway track along given world points (with tangents), joined to the old neighbours before it spawns. */
UCLASS()
class AUTOSUPPORTS_API UAutoSupportsTrackStrategy : public UFGBuildableSpawnStrategy
{
	GENERATED_BODY()
public:
	virtual void PreSpawnBuildable(AFGBuildable* buildable) override;
	TArray<FVector> Points, Arrive, Leave;   // world space
	UPROPERTY() TArray<TObjectPtr<class UFGRailroadTrackConnectionComponent>> Join0;
	UPROPERTY() TArray<TObjectPtr<class UFGRailroadTrackConnectionComponent>> Join1;
};

/**
 * Auto supports for what the player builds:
 *  - railway tracks get a T-column (stem + crossbar under the rails) every TrackSpacing,
 *  - foundations, ramps and walkways get a stem under the middle unless another support stands within FoundationSpacing,
 * down to the real ground (trees, buildings and volumes looked through; over deep water 3 m into it), only where it
 * stands at least MinSupportHeight high and nothing built is right under it.
 * Build gun lift: aimed at the ground, foundations / walkways / tracks come up LiftHeight, so nothing lies on the
 * terrain and no anchor is needed. Aimed at something already built, the game snaps as usual.
 * Settings in Game.ini, section [/Script/AutoSupports.AutoSupportsSubsystem].
 */
UCLASS(Config = Game)
class AUTOSUPPORTS_API UAutoSupportsSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	UPROPERTY(Config) bool bEnabled = true;
	UPROPERTY(Config) bool bLift = true;
	UPROPERTY(Config) float LiftHeight = 300.f;
	UPROPERTY(Config) float MinSupportHeight = 150.f;
	UPROPERTY(Config) float TrackSpacing = 2400.f;
	UPROPERTY(Config) float FoundationSpacing = 1200.f;
	/** a track crossing over another one passes this high over its rails (trains fit under) */
	UPROPERTY(Config) float CrossClearance = 900.f;
	/** aimed at nothing, place at the height of the last build (or FreeDistance ahead) */
	UPROPERTY(Config) bool bFreePlacement = true;
	UPROPERTY(Config) float FreeDistance = 3000.f;
	/** along a cliff edge: steel beams out of the cliff face instead of a column, where the drop is at least CliffDrop */
	UPROPERTY(Config) bool bCliffBrackets = true;
	UPROPERTY(Config) float CliffDrop = 1200.f;
	/** how far sideways the cliff face may be */
	UPROPERTY(Config) float CliffReach = 1500.f;

private:
	void Scan();
	/** supports under one foundation / walkway (its underside middle), or along one track; the count built */
	int32 SupportFoundation(const FVector& Top, double Yaw, const AActor* Own);
	int32 SupportTrack(class USplineComponent* Spline, const AActor* Own);
	/** the supports the build gun's hologram would get: shown, and their cost put on its bill */
	void UpdatePreview();
	/** 0 = ground found (OutZ), 1 = something built right under it (already carried), -1 = nothing found */
	int32 GroundBelow(const FVector& From, double CarriedGap, double& OutZ, const AActor* Ignore = nullptr) const;
	/** plans the blocks and builds them only if none stands in a train's way; false if it did not build */
	bool BuildSupport(const FVector& Top, double Yaw, double Ground, bool bCrossbar, const AActor* Own);
	bool BuildCliffBracket(const FVector& Top, const FVector& Dir, double Ground, const AActor* Own);
	/** takes the supports' share of the cost (recipe, times); false if the player does not have it */
	bool Pay(const TArray<TPair<TSubclassOf<UFGRecipe>, int32>>& Bill);
	bool SupportNear(const FVector& At, double Radius) const;
	void Place(const TCHAR* Name, const FVector& At, double Yaw);
	/** a new track: re-laid with free ends LiftHeight over the ground and CrossClearance over / under tracks it crosses */
	bool LiftTrack(class AFGBuildableRailroadTrack* Track);
	void ClearSupportsAlong(class AFGBuildableRailroadTrack* Track, bool bOwn);
	/** re-lays the track owning Comp with that end moved to NewZ; returns the new track's connection there */
	class UFGRailroadTrackConnectionComponent* SetNeighbourEnd(class UFGRailroadTrackConnectionComponent* Comp, double NewZ);
	bool FindRecipe(const FString& Name, TSubclassOf<UFGRecipe>& OutRecipe, TSubclassOf<AFGBuildable>& OutClass);

	FTSTicker::FDelegateHandle Ticker;
	float Clock = 0.f;
	bool bPrimed = false;
	TSet<FName> KnownTracks;
	TMap<TSubclassOf<AFGBuildable>, TBitArray<>> SeenInstances;
	TArray<FVector2D> Placed;
	// planning (preview): Place / Pay record here instead of building
	struct FPlanned { TSubclassOf<AFGBuildable> Class; TSubclassOf<UFGRecipe> Recipe; FTransform Where; double Length; };
	bool bPlanning = false;
	TArray<FPlanned> Planned;
	TArray<TPair<TSubclassOf<UFGRecipe>, int32>> PlanBill;
	float PreviewClock = 0.f;
	UPROPERTY() TArray<TObjectPtr<class AFGHologram>> PreviewHolos;
	UPROPERTY() TArray<TSubclassOf<UFGRecipe>> PreviewRecipes;
	TMap<FString, TPair<TSubclassOf<UFGRecipe>, TSubclassOf<AFGBuildable>>> RecipeCache;
};
