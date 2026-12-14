#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Configuration/ModConfiguration.h"
#include "AutoSupportsSettings.generated.h"

/** How much of the full build cost the automatic supports take from the player. */
UENUM()
enum class EAutoSupportsCost : uint8
{
	// the shipped game shows the names themselves (display names are editor-only)
	Free,
	Pct25,
	Pct50,
	Pct75,
	Pct100
};

/** The mod's page in the game's Mods menu (its properties are made in UAutoSupportsSettings::Initialize). */
UCLASS()
class AUTOSUPPORTS_API UAutoSupportsModConfig : public UModConfiguration
{
	GENERATED_BODY()
};

/** Registers the Mods menu page and reads it. */
UCLASS()
class AUTOSUPPORTS_API UAutoSupportsSettings : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** share of the full cost the supports take, 0..1 */
	static double CostShare(const UObject* WorldContext);
};
