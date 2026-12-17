#pragma once

#include "CoreMinimal.h"
#include "AbilitySystem/Ability/AshenOathCombatAbility.h"
#include "Engine/EngineTypes.h"
#include "TimerManager.h"
#include "AshenOathBossSoulStarAbility.generated.h"

class AAshenOathBossCharacter;
class AAshenOathSoulStar;
class UAshenOathBossSoulStarActionData;
class UAbilityTask_PlayMontageAndWait;
class UAnimMontage;
class UAnimSequence;
class UNiagaraComponent;

UCLASS()
class ASHENOATH_API UAshenOathBossSoulStarAbility : public UAshenOathCombatAbility
{
	GENERATED_BODY()

public:
	static constexpr float LandingBlendOutSeconds = 0.24f;

	UAshenOathBossSoulStarAbility();

protected:
	virtual bool CanActivateAbility(
		FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayTagContainer* SourceTags,
		const FGameplayTagContainer* TargetTags,
		FGameplayTagContainer* OptionalRelevantTags) const override;

	virtual void ActivateAbility(
		FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo,
		const FGameplayEventData* TriggerEventData) override;

	virtual void EndAbility(
		FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo,
		bool bReplicateEndAbility,
		bool bWasCancelled) override;

private:
	enum class EFlightPhase : uint8
	{
		Grounded,
		Rising,
		Hovering,
		Landing
	};

	UFUNCTION()
	void HandleSummonCompleted();

	UFUNCTION()
	void HandleSummonInterrupted();

	UFUNCTION()
	void HandleSoulStarDestroyed(AActor* DestroyedActor);

	bool SpawnSoulStar(AAshenOathBossCharacter& Boss, const UAshenOathBossSoulStarActionData& ActionData);

	void StartFlight(AAshenOathBossCharacter& Boss, EFlightPhase Phase);

	void UpdateFlight();

	void CompleteLanding(AAshenOathBossCharacter& Boss, const FVector& GroundLocation);

	bool PlayFlightAnimation(
		UAnimSequence* Animation, float PhaseDuration = 0.0f, float StartTime = 0.0f, float EndTime = 0.0f,
		bool bLoop = false);
	void StopDescentTrail();

	void FinishCast(bool bWasCancelled);

	UPROPERTY(Transient)
	TObjectPtr<UAbilityTask_PlayMontageAndWait> MontageTask;

	UPROPERTY(Transient)
	TObjectPtr<AAshenOathSoulStar> ActiveSoulStar;

	UPROPERTY(Transient)
	TObjectPtr<const UAshenOathBossSoulStarActionData> ActiveActionData;

	TWeakObjectPtr<UAnimMontage> FlightMontage;
	TWeakObjectPtr<UNiagaraComponent> DescentTrail;
	TWeakObjectPtr<AActor> CombatTarget;

	FTimerHandle FlightTimer;
	FVector ArenaCenter = FVector::ZeroVector;
	FVector TakeoffLocation = FVector::ZeroVector;
	FVector HoverLocation = FVector::ZeroVector;
	FVector LandingLocation = FVector::ZeroVector;
	FVector FlightStartLocation = FVector::ZeroVector;
	FVector HoverFacing = FVector::ForwardVector;
	double FlightStartTime = 0.0;
	double TakeoffYaw = 0.0;
	float RiseLiftoffPosition = 0.0f;
	EFlightPhase FlightPhase = EFlightPhase::Grounded;
	EMovementMode SavedMovementMode = MOVE_Walking;
	uint8 SavedCustomMovementMode = 0;
	bool bHasLiftedOff = false;
	bool bOwnsFlightMode = false;
	bool bOwnsInvulnerability = false;
};
