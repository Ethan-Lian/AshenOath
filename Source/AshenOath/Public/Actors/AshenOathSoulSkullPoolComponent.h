#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AshenOathSoulSkullPoolComponent.generated.h"

class AAshenOathSoulSkullProjectile;
class AAshenOathSoulStar;
class UAshenOathBossSoulStarActionData;

UCLASS()
class ASHENOATH_API UAshenOathSoulSkullPoolComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UAshenOathSoulSkullPoolComponent();

	void InitializePool(const UAshenOathBossSoulStarActionData& Action);
	AAshenOathSoulSkullProjectile* Acquire(AAshenOathSoulStar& Star);
	void Release(AAshenOathSoulStar& Star, AAshenOathSoulSkullProjectile& Skull);

protected:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	AAshenOathSoulSkullProjectile* CreateSkull();

	UFUNCTION()
	void HandleDestroyed(AActor* Actor);

	UPROPERTY(Transient)
	TSubclassOf<AAshenOathSoulSkullProjectile> SkullClass;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AAshenOathSoulSkullProjectile>> AllObjects;

	TArray<TWeakObjectPtr<AAshenOathSoulSkullProjectile>> FreeList;
	int32 WarmTarget = 0;
	int32 Capacity = 0;
	int32 Growth = 0;
	int32 Misses = 0;
	int32 WarmFrames = 0;
	double WarmTotalMs = 0.0;
	double WarmMaxMs = 0.0;
};
