#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AshenOathSoulSkullProjectile.generated.h"

class AAshenOathSoulStar;
class UDecalComponent;
class UNiagaraComponent;
class UGameplayEffect;
class UNiagaraSystem;

struct FAshenOathSoulSkullLaunchParams
{
	FVector Origin = FVector::ZeroVector;
	FVector ImpactLocation = FVector::ZeroVector;
	float FlightDurationSeconds = 0.9f;
	float BlastRadius = 80.0f;
	TSubclassOf<UGameplayEffect> DamageEffect;
};

UCLASS()
class ASHENOATH_API AAshenOathSoulSkullProjectile : public AActor
{
	GENERATED_BODY()

public:
	AAshenOathSoulSkullProjectile();

	bool Launch(const FAshenOathSoulSkullLaunchParams& Params);

	virtual void Tick(float DeltaSeconds) override;

private:
	friend class UAshenOathSoulSkullPoolComponent;

	void ResetForPool();

	TWeakObjectPtr<AAshenOathSoulStar> ActiveStar;
	TWeakObjectPtr<UNiagaraComponent> FlightTrail;

	enum class EFlightState : uint8
	{
		Ready,
		Falling,
		Resolved
	};

	void ShowWarning(float RemainingSeconds);
	void ResolveImpact();

	UPROPERTY(VisibleAnywhere, Category = "Soul Skull")
	TObjectPtr<UDecalComponent> WarningDecal;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Skull|Presentation")
	TObjectPtr<UNiagaraSystem> FlightTrailEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Soul Skull|Presentation")
	TObjectPtr<UNiagaraSystem> ImpactEffect;

	UPROPERTY(Transient)
	TSubclassOf<UGameplayEffect> DamageEffect;

	EFlightState FlightState = EFlightState::Ready;
	FVector StartLocation = FVector::ZeroVector;
	FVector ImpactLocation = FVector::ZeroVector;
	double LaunchTimeSeconds = 0.0;
	float FlightDurationSeconds = 0.0f;
	float BlastRadius = 0.0f;
};
