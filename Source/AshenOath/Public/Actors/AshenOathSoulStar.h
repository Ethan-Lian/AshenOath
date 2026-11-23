#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "AshenOathSoulStar.generated.h"

class AAshenOathSoulSkullProjectile;
class UAshenOathBossSoulStarActionData;
struct FAshenOathSoulSkullLaunchParams;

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

	bool IsInFinale() const;

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintImplementableEvent, Category = "Soul Star")
	void OnFinaleBurst(int32 VisualSkullCount);

private:
	enum class EPhase : uint8
	{
		Ready,
		Bombarding,
		ReleasingFinale,
		Draining
	};

	void EndBombardment();
	void SpawnNextSkull();
	void LaunchFinaleWave();
	void SpawnSkull(const FAshenOathSoulSkullLaunchParams& LaunchParams);
	bool TryPickImpactLocationInCircle(
		const FVector& SampleCenter,
		float SampleRadius,
		FVector& OutImpactLocation,
		const FVector& ExclusionCenter = FVector::ZeroVector,
		float ExclusionRadius = 0.0f) const;

	UFUNCTION()
	void HandleSkullDestroyed(AActor* DestroyedActor);

	UPROPERTY(Transient)
	TObjectPtr<const UAshenOathBossSoulStarActionData> ActiveActionData;

	FVector ArenaCenter = FVector::ZeroVector;
	TWeakObjectPtr<AActor> Target;
	TArray<TWeakObjectPtr<AAshenOathSoulSkullProjectile>> ActiveSkulls;
	FTimerHandle BombardmentTimer;
	FTimerHandle SpawnTimer;
	EPhase Phase = EPhase::Ready;
};
