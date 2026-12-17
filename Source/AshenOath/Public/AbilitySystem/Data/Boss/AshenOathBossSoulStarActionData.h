#pragma once

#include "CoreMinimal.h"
#include "AbilitySystem/Data/AshenOathActionData.h"
#include "AshenOathBossSoulStarActionData.generated.h"

class AAshenOathSoulSkullProjectile;
class AAshenOathSoulStar;
class UAnimSequence;
class UGameplayEffect;
class UNiagaraSystem;

UCLASS()
class ASHENOATH_API UAshenOathBossSoulStarActionData : public UAshenOathActionData
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Soul Star")
	TSubclassOf<AAshenOathSoulStar> StarClass;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star")
	float StarHeight = 2000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star")
	float BombardmentDurationSeconds = 10.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Flight", meta = (ClampMin = "0.0", Units = "cm"))
	float HoverForwardOffset = 300.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Flight", meta = (ClampMin = "0.0", Units = "cm"))
	float HoverBelowStar = 400.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Flight", meta = (ClampMin = "0.01", Units = "s"))
	float RiseDuration = 1.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Flight", meta = (ClampMin = "0.01", Units = "s"))
	float LandingDuration = 0.75f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation")
	TObjectPtr<UAnimSequence> RiseAnimation;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation", meta = (ClampMin = "0.0", Units = "s"))
	float RiseAnimationStartTime = 0.5f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation", meta = (ClampMin = "0.0", Units = "s"))
	float RiseAnimationEndTime = 1.5f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation")
	TObjectPtr<UAnimSequence> HoverAnimation;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation")
	TObjectPtr<UAnimSequence> DescentAnimation;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation")
	TObjectPtr<UNiagaraSystem> TakeoffEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Star|Presentation")
	TObjectPtr<UNiagaraSystem> DescentTrailEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain", meta = (ClampMin = "1"))
	int32 SkullsPerBatch = 4;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain", meta = (ClampMin = "0.01", Units = "s"))
	float SkullBatchIntervalSeconds = 0.5f;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Rain", meta = (ClampMin = "0.01", Units = "s"))
	float SkullFlightDurationSeconds = 2.0f;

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
};
