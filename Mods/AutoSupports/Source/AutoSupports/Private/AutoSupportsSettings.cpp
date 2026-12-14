#include "AutoSupportsSettings.h"
#include "Configuration/ConfigManager.h"
#include "Configuration/Properties/WidgetExtension/CP_Integer.h"
#include "Configuration/Properties/WidgetExtension/CP_Section.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

namespace
{
	const FString AutoSupportsCostKey = TEXT("Cost");
	FConfigId MakeAutoSupportsConfigId() { FConfigId C; C.ModReference = TEXT("AutoSupports"); return C; }
	const FConfigId AutoSupportsConfigId = MakeAutoSupportsConfigId();
}

void UAutoSupportsSettings::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UConfigManager* Manager = Collection.InitializeDependency<UConfigManager>();
	// SML's own property classes carry the menu widgets
	UClass* SectionClass = LoadClass<UCP_Section>(nullptr, TEXT("/SML/Interface/UI/Menu/Mods/ConfigProperties/BP_ConfigPropertySection.BP_ConfigPropertySection_C"));
	UClass* IntegerClass = LoadClass<UCP_Integer>(nullptr, TEXT("/SML/Interface/UI/Menu/Mods/ConfigProperties/BP_ConfigPropertyInteger.BP_ConfigPropertyInteger_C"));
	if (!Manager || !SectionClass || !IntegerClass) return;
	UAutoSupportsModConfig* Config = GetMutableDefault<UAutoSupportsModConfig>();
	if (!Config->RootSection)
	{
		Config->ConfigId = AutoSupportsConfigId;
		Config->DisplayName = FText::FromString(TEXT("AutoSupports"));
		Config->Description = FText::FromString(TEXT("Автоматические опоры под пути, фундаменты и дорожки"));
		UCP_Section* Root = NewObject<UCP_Section>(Config, SectionClass, TEXT("RootSection"));
		UCP_Integer* Cost = NewObject<UCP_Integer>(Root, IntegerClass, *AutoSupportsCostKey);
		Cost->DisplayName = FText::FromString(TEXT("Стоимость опор"));
		Cost->Tooltip = FText::FromString(TEXT("Сколько ресурсов от полной цены деталей забирают опоры, которые мод строит сам (из инвентаря и хранилища). Не хватает ресурсов — опора не строится."));
		Cost->WidgetType = ECP_IntegerWidgetType::CPI_Enum;
		Cost->EnumClass = StaticEnum<EAutoSupportsCost>();
		Cost->MinValue = 0;
		Cost->MaxValue = 4;
		Cost->DefaultValue = Cost->Value = 0;
		Cost->bRequiresWorldReload = false;      // can be changed while playing
		Root->bRequiresWorldReload = false;
		Root->SectionProperties.Add(AutoSupportsCostKey, Cost);
		Config->RootSection = Root;
	}
	Manager->RegisterModConfiguration(UAutoSupportsModConfig::StaticClass());
}

double UAutoSupportsSettings::CostShare(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const UConfigManager* Manager = Game ? Game->GetSubsystem<UConfigManager>() : nullptr;
	const UConfigPropertySection* Root = Manager ? Manager->GetConfigurationRootSection(AutoSupportsConfigId) : nullptr;
	const UConfigPropertyInteger* Cost = Root ? Cast<UConfigPropertyInteger>(Root->SectionProperties.FindRef(AutoSupportsCostKey)) : nullptr;
	return Cost ? FMath::Clamp(Cost->Value, 0, 4) * 0.25 : 0.0;
}
