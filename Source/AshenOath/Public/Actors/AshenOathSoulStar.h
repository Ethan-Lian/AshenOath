#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "AshenOathSoulStar.generated.h"

class AAshenOathSoulSkullProjectile;
class UAshenOathBossSoulStarActionData;
class UAshenOathSoulSkullPoolComponent;

UCLASS()
class ASHENOATH_API AAshenOathSoulStar : public AActor
{
	GENERATED_BODY()

public:
	AAshenOathSoulStar();

	bool StartBombardment(
		const UAshenOathBossSoulStarActionData* ActionData,
		const FVector& ArenaCenter,
		AActor* Target);

	void HandleSkullFinished(AAshenOathSoulSkullProjectile& Skull);

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintImplementableEvent, Category = "Soul Star")
	void OnBombardmentEnded();

private:
	enum class EPhase : uint8
	{
		Ready,
		Bombarding,
		Draining
	};

	void EndBombardment();
	void SpawnSkullBatch();
	void SpawnSkull();
	bool TryPickImpactLocationInCircle(
		const FVector& SampleCenter,
		float SampleRadius,
		FVector& OutImpactLocation) const;

	TWeakObjectPtr<UAshenOathSoulSkullPoolComponent> SkullPool;

	UPROPERTY(Transient)
	TObjectPtr<const UAshenOathBossSoulStarActionData> ActiveActionData;

	FVector ArenaCenter = FVector::ZeroVector;
	TWeakObjectPtr<AActor> Target;
	TArray<TWeakObjectPtr<AAshenOathSoulSkullProjectile>> ActiveSkulls;
	FTimerHandle BombardmentTimer;
	FTimerHandle SpawnTimer;
	EPhase Phase = EPhase::Ready;
};
