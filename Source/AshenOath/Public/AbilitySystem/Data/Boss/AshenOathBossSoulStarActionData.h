#pragma once

#include "CoreMinimal.h"
#include "AbilitySystem/Data/AshenOathActionData.h"
#include "AshenOathBossSoulStarActionData.generated.h"

class AAshenOathSoulSkullProjectile;
class UGameplayEffect;

UCLASS()
class ASHENOATH_API UAshenOathBossSoulStarActionData : public UAshenOathActionData
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Soul Star")
	float StarHeight = 2000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star")
	float BombardmentDurationSeconds = 10.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	float SkullsPerSecond = 8.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	float ArenaRadius = 0.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	float PlayerBiasRadius = 400.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	float PlayerBiasChance = 0.3f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	TSubclassOf<AAshenOathSoulSkullProjectile> SkullClass;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain")
	TSubclassOf<UGameplayEffect> DamageEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Finale", meta = (ClampMin = "0"))
	int32 FinaleVisualSkullCount = 160;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Finale", meta = (ClampMin = "0"))
	int32 FinaleImpactSkullCount = 12;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Finale", meta = (ClampMin = "0.0", Units = "cm"))
	float FinaleSafeRadius = 180.0f;
};
