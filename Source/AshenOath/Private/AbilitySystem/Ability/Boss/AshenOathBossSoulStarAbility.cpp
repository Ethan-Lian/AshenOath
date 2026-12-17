#include "AbilitySystem/Ability/Boss/AshenOathBossSoulStarAbility.h"

#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "AbilitySystem/Data/Boss/AshenOathBossSoulStarActionData.h"
#include "AbilitySystemComponent.h"
#include "Actors/AshenOathSoulSkullProjectile.h"
#include "Actors/AshenOathSoulStar.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/AshenOathBossCharacter.h"
#include "Characters/AshenOathPlayerCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Game/AshenOathGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayEffect.h"
#include "GameplayTags/AshenOathGameplayTags.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"

namespace
{
	const FName SoulStarLiftoffMarker(TEXT("SoulStarLiftoff"));

	void SpawnGroundEffect(const AAshenOathBossCharacter& Boss, UNiagaraSystem* Effect, const FVector& Location)
	{
		if (Effect && Boss.GetNetMode() != NM_DedicatedServer)
		{
			UNiagaraFunctionLibrary::SpawnSystemAtLocation(
				&Boss, Effect, Location, FRotator::ZeroRotator, FVector::OneVector, true, true, ENCPoolMethod::AutoRelease);
		}
	}

	bool CanSummon(
		const AAshenOathBossCharacter& Boss,
		const UAshenOathBossSoulStarActionData* ActionData,
		const AActor* Target)
	{
		const UWorld* World = Boss.GetWorld();
		const AAshenOathGameMode* GameMode = World ? World->GetAuthGameMode<AAshenOathGameMode>() : nullptr;
		const AActor* Anchor = Boss.GetSoulStarArenaAnchor();
		return GameMode && GameMode->IsCombatActive() && Boss.IsCurrentCombatTarget(Target) &&
			IsValid(Anchor) && Anchor->GetWorld() == World && !Anchor->GetActorLocation().ContainsNaN() &&
			ActionData && ActionData->Montage && ActionData->StarClass && ActionData->SkullClass && ActionData->DamageEffect &&
			FMath::IsFinite(ActionData->PlayRate) && ActionData->PlayRate > 0.0f &&
			(ActionData->StartSection.IsNone() || ActionData->Montage->IsValidSectionName(ActionData->StartSection)) &&
			FMath::IsFinite(ActionData->StarHeight) && ActionData->StarHeight > 0.0f &&
			FMath::IsFinite(ActionData->ArenaRadius) && ActionData->ArenaRadius > 0.0f &&
			FMath::IsFinite(ActionData->HoverForwardOffset) && ActionData->HoverForwardOffset >= 0.0f &&
			FMath::IsFinite(ActionData->HoverBelowStar) && ActionData->HoverBelowStar >= 0.0f &&
			ActionData->HoverBelowStar < ActionData->StarHeight &&
			FMath::IsFinite(ActionData->RiseDuration) && ActionData->RiseDuration > 0.0f &&
			FMath::IsFinite(ActionData->LandingDuration) && ActionData->LandingDuration > 0.0f;
	}
}

UAshenOathBossSoulStarAbility::UAshenOathBossSoulStarAbility()
{
	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(AshenOathGameplayTags::Ability_Action);
	AssetTags.AddTag(AshenOathGameplayTags::Ability_Action_BossSoulStar);
	SetAssetTags(AssetTags);
}

bool UAshenOathBossSoulStarAbility::CanActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayTagContainer* SourceTags,
	const FGameplayTagContainer* TargetTags,
	FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const UAshenOathBossSoulStarActionData* ActionData =
		Cast<UAshenOathBossSoulStarActionData>(ResolveActionData(Handle, ActorInfo));
	const AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(ActorInfo->AvatarActor.Get());
	return Boss && ActorInfo->GetAnimInstance() && CanSummon(*Boss, ActionData, UGameplayStatics::GetPlayerPawn(Boss, 0));
}

void UAshenOathBossSoulStarAbility::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	const UAshenOathBossSoulStarActionData* ActionData =
		Cast<UAshenOathBossSoulStarActionData>(ResolveActionData(Handle, ActorInfo));
	AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(ActorInfo->AvatarActor.Get());
	AActor* Target = Boss ? UGameplayStatics::GetPlayerPawn(Boss, 0) : nullptr;
	UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
	if (!Boss || !ASC || !CanSummon(*Boss, ActionData, Target))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	ActiveActionData = ActionData;
	CombatTarget = Target;
	ArenaCenter = Boss->GetSoulStarArenaAnchor()->GetActorLocation();
	bOwnsInvulnerability = true;
	ASC->AddLooseGameplayTag(AshenOathGameplayTags::State_Invulnerable);
	if (!IsActive() || !bOwnsInvulnerability)
	{
		return;
	}
	if (AAshenOathPlayerCharacter* Player = Cast<AAshenOathPlayerCharacter>(Target))
	{
		Player->RequestClearLockOn();
		if (!IsActive() || !bOwnsInvulnerability)
		{
			return;
		}
	}

	UAbilityTask_PlayMontageAndWait* Task = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(
		this, TEXT("BossSoulStarSummon"), ActionData->Montage, ActionData->PlayRate, ActionData->StartSection,
		true, 1.0f, 0.0f, true);
	if (!Task)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	MontageTask = Task;
	Task->OnCompleted.AddDynamic(this, &ThisClass::HandleSummonCompleted);
	Task->OnInterrupted.AddDynamic(this, &ThisClass::HandleSummonInterrupted);
	Task->OnCancelled.AddDynamic(this, &ThisClass::HandleSummonInterrupted);
	Task->ReadyForActivation();

	if (!IsActive() || MontageTask != Task)
	{
		return;
	}

	if (!ASC->IsAnimatingAbility(this) || ASC->GetCurrentMontage() != ActionData->Montage)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	ResetCostApplicationResult();
	const bool bCommitAccepted = CommitAbility(Handle, ActorInfo, ActivationInfo);
	if (IsActive() && MontageTask == Task && (!bCommitAccepted || !DidCostApplicationSucceed()))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
	}
}

void UAshenOathBossSoulStarAbility::HandleSummonCompleted()
{
	if (!IsActive() || !MontageTask || !ActiveActionData)
	{
		return;
	}

	MontageTask = nullptr;
	AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(GetAvatarActorFromActorInfo());
	const AActor* Target = CombatTarget.Get();
	if (!Boss || !Boss->IsCurrentCombatTarget(Target) || !SpawnSoulStar(*Boss, *ActiveActionData))
	{
		FinishCast(true);
		return;
	}

	TakeoffLocation = Boss->GetActorLocation();
	HoverFacing = (Target->GetActorLocation() - ArenaCenter).GetSafeNormal2D();
	if (HoverFacing.IsNearlyZero())
	{
		HoverFacing = Boss->GetActorForwardVector().GetSafeNormal2D();
	}
	HoverLocation = ArenaCenter + HoverFacing * ActiveActionData->HoverForwardOffset +
		FVector::UpVector * (ActiveActionData->StarHeight - ActiveActionData->HoverBelowStar);

	UCharacterMovementComponent* Movement = Boss->GetCharacterMovement();
	SavedMovementMode = Movement->MovementMode;
	SavedCustomMovementMode = Movement->CustomMovementMode;
	bOwnsFlightMode = true;
	Movement->StopMovementImmediately();
	Movement->SetMovementMode(MOVE_Flying);
	if (IsActive() && bOwnsFlightMode)
	{
		StartFlight(*Boss, EFlightPhase::Rising);
	}
}

void UAshenOathBossSoulStarAbility::HandleSummonInterrupted()
{
	if (IsActive() && MontageTask)
	{
		FinishCast(true);
	}
}

bool UAshenOathBossSoulStarAbility::SpawnSoulStar(
	AAshenOathBossCharacter& Boss, const UAshenOathBossSoulStarActionData& ActionData)
{
	const FTransform SpawnTransform(ArenaCenter + FVector::UpVector * ActionData.StarHeight);
	AAshenOathSoulStar* Star = Boss.GetWorld()->SpawnActorDeferred<AAshenOathSoulStar>(
		ActionData.StarClass, SpawnTransform, &Boss, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!IsValid(Star))
	{
		return false;
	}
	if (!IsActive())
	{
		Star->Destroy();
		return false;
	}

	// Blueprint construction and BeginPlay can end the match synchronously.
	ActiveSoulStar = Star;
	Star->OnDestroyed.AddDynamic(this, &ThisClass::HandleSoulStarDestroyed);
	Star->FinishSpawning(SpawnTransform);
	return IsActive() && ActiveSoulStar == Star && !Star->IsActorBeingDestroyed();
}

void UAshenOathBossSoulStarAbility::StartFlight(AAshenOathBossCharacter& Boss, const EFlightPhase Phase)
{
	FlightPhase = Phase;
	FlightStartLocation = Boss.GetActorLocation();
	FlightStartTime = Boss.GetWorld()->GetTimeSeconds();
	FTimerManagerTimerParameters Parameters;
	Parameters.bLoop = true;
	Parameters.bMaxOncePerFrame = true;
	Boss.GetWorldTimerManager().SetTimer(FlightTimer, this, &ThisClass::UpdateFlight, 1.0f / 60.0f, Parameters);

	if (Phase == EFlightPhase::Rising)
	{
		TakeoffYaw = Boss.GetActorRotation().Yaw;
		RiseLiftoffPosition = ActiveActionData->RiseAnimationStartTime;
		bHasLiftedOff = false;
		if (UAnimSequence* Animation = ActiveActionData->RiseAnimation)
		{
			if (!PlayFlightAnimation(Animation, ActiveActionData->RiseDuration, ActiveActionData->RiseAnimationStartTime,
				ActiveActionData->RiseAnimationEndTime))
			{
				if (IsActive() && FlightPhase == Phase)
				{
					FinishCast(true);
				}
				return;
			}
			const float ClipEnd = FlightMontage->GetPlayLength();
			for (const FAnimSyncMarker& Marker : Animation->AuthoredSyncMarkers)
			{
				if (Marker.MarkerName == SoulStarLiftoffMarker && Marker.Time >= RiseLiftoffPosition && Marker.Time < ClipEnd)
				{
					RiseLiftoffPosition = Marker.Time;
					break;
				}
			}
		}
		return;
	}

	PlayFlightAnimation(ActiveActionData->DescentAnimation, ActiveActionData->LandingDuration);
	if (IsActive() && FlightPhase == Phase && ActiveActionData->DescentTrailEffect &&
		Boss.GetNetMode() != NM_DedicatedServer)
	{
		UNiagaraComponent* Trail = UNiagaraFunctionLibrary::SpawnSystemAttached(
			ActiveActionData->DescentTrailEffect, Boss.GetRootComponent(), NAME_None, FVector::ZeroVector,
			FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, /*bAutoDestroy=*/true, /*bAutoActivate=*/false);
		if (Trail)
		{
			DescentTrail = Trail;
			Trail->SetVariableFloat(TEXT("User.SpawnRateDots"), 0.0f);
			Trail->SetVariableFloat(TEXT("User.MultiplyLifetime"), 0.45f);
			Trail->Activate();
		}
	}
}

void UAshenOathBossSoulStarAbility::UpdateFlight()
{
	AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(GetAvatarActorFromActorInfo());
	if (!IsValid(Boss) || !ActiveActionData)
	{
		FinishCast(true);
		return;
	}

	const EFlightPhase Phase = FlightPhase;
	const bool bRising = Phase == EFlightPhase::Rising;
	const double Duration = bRising ? ActiveActionData->RiseDuration : ActiveActionData->LandingDuration;
	double Alpha = FMath::Clamp((Boss->GetWorld()->GetTimeSeconds() - FlightStartTime) / Duration, 0.0, 1.0);
	if (bRising && ActiveActionData->RiseAnimation)
	{
		UAnimInstance* AnimInstance = GetCurrentActorInfo()->GetAnimInstance();
		const UAnimMontage* Montage = FlightMontage.Get();
		const FAnimMontageInstance* Instance = AnimInstance && Montage ? AnimInstance->GetActiveInstanceForMontage(Montage) : nullptr;
		if (!Instance)
		{
			FinishCast(true);
			return;
		}

		// The rise montage holds its final pose until the hover montage takes over the slot.
		const float ClipEnd = Montage->GetPlayLength();
		const float Position = Instance->GetPosition();
		Alpha = FMath::IsNearlyEqual(Position, ClipEnd, UE_KINDA_SMALL_NUMBER)
			? 1.0
			: FMath::Clamp((Position - RiseLiftoffPosition) / (ClipEnd - RiseLiftoffPosition), 0.0f, 1.0f);
	}
	if (bRising && Alpha <= 0.0)
	{
		return;
	}
	if (bRising && !bHasLiftedOff)
	{
		bHasLiftedOff = true;
		SpawnGroundEffect(*Boss, ActiveActionData->TakeoffEffect, Boss->GetCharacterMovement()->GetActorFeetLocation());
		if (!IsActive() || FlightPhase != Phase)
		{
			return;
		}
	}

	const FVector Destination = bRising ? HoverLocation : LandingLocation;
	const double TravelAlpha = bRising ? FMath::SmoothStep(0.0, 1.0, Alpha) : Alpha;
	FVector NextLocation = FMath::Lerp(FlightStartLocation, Destination, TravelAlpha);
	FRotator NextRotation = Boss->GetActorRotation();
	if (bRising)
	{
		// Respond to the push-off immediately, then shed vertical speed before hovering.
		const double HeightAlpha = Alpha + Alpha * Alpha * (1.0 - Alpha);
		NextLocation.Z = FMath::Lerp(FlightStartLocation.Z, Destination.Z, HeightAlpha);
		const double HoverYaw = HoverFacing.Rotation().Yaw;
		NextRotation = FRotator(0.0, TakeoffYaw + FMath::FindDeltaAngleDegrees(TakeoffYaw, HoverYaw) * TravelAlpha, 0.0);
	}

	FHitResult Hit;
	Boss->SetActorLocationAndRotation(NextLocation, NextRotation, true, &Hit);
	if (!IsActive() || FlightPhase != Phase)
	{
		return;
	}
	if (Hit.bBlockingHit)
	{
		if (!bRising && Boss->GetCharacterMovement()->IsWalkable(Hit))
		{
			FinishCast(false);
		}
		else
		{
			FinishCast(true);
		}
		return;
	}
	if (Alpha < 1.0)
	{
		return;
	}
	if (!bRising)
	{
		FinishCast(false);
		return;
	}

	Boss->GetWorldTimerManager().ClearTimer(FlightTimer);
	FlightPhase = EFlightPhase::Hovering;
	PlayFlightAnimation(ActiveActionData->HoverAnimation, 0.0f, 0.0f, 0.0f, /*bLoop=*/true);
	if (IsActive() && FlightPhase == EFlightPhase::Hovering &&
		(!IsValid(ActiveSoulStar) || !ActiveSoulStar->StartBombardment(ActiveActionData, ArenaCenter, CombatTarget.Get())))
	{
		FinishCast(true);
	}
}

bool UAshenOathBossSoulStarAbility::PlayFlightAnimation(
	UAnimSequence* Animation, const float PhaseDuration, const float StartTime, const float EndTime, const bool bLoop)
{
	UAnimInstance* AnimInstance = GetCurrentActorInfo()->GetAnimInstance();
	if (!Animation || !AnimInstance || ActiveActionData->Montage->SlotAnimTracks.IsEmpty())
	{
		return false;
	}

	const float Length = Animation->GetPlayLength();
	const float ClipEnd = EndTime > 0.0f ? FMath::Min(EndTime, Length) : Length;
	if (StartTime >= ClipEnd)
	{
		return false;
	}

	const FName Slot = ActiveActionData->Montage->SlotAnimTracks[0].SlotName;
	UAnimMontage* Montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage_WithFractionalLoops(
		Animation, Slot, 0.10f, 0.14f, ClipEnd / Length);
	if (!Montage)
	{
		return false;
	}
	if (PhaseDuration > 0.0f)
	{
		// Hold the flight pose until the ability changes phase or ends.
		Montage->bEnableAutoBlendOut = false;
	}

	const TWeakObjectPtr<UAnimMontage> PreviousMontage = FlightMontage;
	FlightMontage = Montage;
	const float PlayRate = PhaseDuration > 0.0f ? (ClipEnd - StartTime) / PhaseDuration : 1.0f;
	const float PlayedLength = AnimInstance->Montage_Play(
		Montage, PlayRate, EMontagePlayReturnType::MontageLength, StartTime);
	if (!IsActive() || FlightMontage != Montage)
	{
		return false;
	}
	if (PlayedLength <= 0.0f)
	{
		FlightMontage = PreviousMontage;
		return false;
	}
	if (bLoop)
	{
		const FName Section = Montage->GetSectionName(0);
		AnimInstance->Montage_SetNextSection(Section, Section, Montage);
	}
	return true;
}

void UAshenOathBossSoulStarAbility::StopDescentTrail()
{
	UNiagaraComponent* Trail = DescentTrail.Get();
	DescentTrail.Reset();
	if (Trail)
	{
		Trail->Deactivate();
	}
}

void UAshenOathBossSoulStarAbility::HandleSoulStarDestroyed(AActor* DestroyedActor)
{
	if (DestroyedActor != ActiveSoulStar)
	{
		return;
	}

	ActiveSoulStar = nullptr;
	AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(GetAvatarActorFromActorInfo());
	if (!IsActive() || !IsValid(Boss) || !bOwnsFlightMode)
	{
		return;
	}

	const UCharacterMovementComponent* Movement = Boss->GetCharacterMovement();
	const UCapsuleComponent* Capsule = Boss->GetCapsuleComponent();
	const double ProbeHeight = FMath::Max(Boss->GetActorLocation().Z,
		ArenaCenter.Z + Capsule->GetScaledCapsuleHalfHeight() + Movement->MaxStepHeight);
	const FVector ProbeStart(ArenaCenter.X, ArenaCenter.Y, ProbeHeight);
	const float FloorSearchDistance = ProbeHeight - ArenaCenter.Z;
	FFindFloorResult Floor;
	Movement->ComputeFloorDist(ProbeStart, FloorSearchDistance, FloorSearchDistance, Floor, Capsule->GetScaledCapsuleRadius());
	if (!Floor.IsWalkableFloor())
	{
		FinishCast(true);
		return;
	}

	const float FloorClearance = (UCharacterMovementComponent::MIN_FLOOR_DIST + UCharacterMovementComponent::MAX_FLOOR_DIST) * 0.5f;
	LandingLocation = ProbeStart + FVector::UpVector * (FloorClearance - Floor.GetDistanceToFloor());
	StartFlight(*Boss, EFlightPhase::Landing);
}

void UAshenOathBossSoulStarAbility::FinishCast(const bool bWasCancelled)
{
	if (IsActive())
	{
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfo(), true, bWasCancelled);
	}
}

void UAshenOathBossSoulStarAbility::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const bool bReplicateEndAbility,
	const bool bWasCancelled)
{
	if (!IsEndAbilityValid(Handle, ActorInfo))
	{
		return;
	}

	if (UAbilityTask_PlayMontageAndWait* Task = MontageTask.Get())
	{
		MontageTask = nullptr;
		Task->OnCompleted.RemoveDynamic(this, &ThisClass::HandleSummonCompleted);
		Task->OnInterrupted.RemoveDynamic(this, &ThisClass::HandleSummonInterrupted);
		Task->OnCancelled.RemoveDynamic(this, &ThisClass::HandleSummonInterrupted);
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlightTimer);
	}
	AAshenOathSoulStar* Star = ActiveSoulStar.Get();
	const bool bLanded = !bWasCancelled && FlightPhase == EFlightPhase::Landing;
	ActiveSoulStar = nullptr;
	ActiveActionData = nullptr;
	CombatTarget.Reset();
	FlightPhase = EFlightPhase::Grounded;
	StopDescentTrail();
	UAnimMontage* Montage = FlightMontage.Get();
	FlightMontage.Reset();
	if (UAnimInstance* AnimInstance = ActorInfo->GetAnimInstance(); Montage && AnimInstance)
	{
		AnimInstance->Montage_Stop(bLanded ? LandingBlendOutSeconds : 0.12f, Montage);
	}
	if (IsValid(Star))
	{
		Star->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleSoulStarDestroyed);
	}

	if (bOwnsFlightMode)
	{
		bOwnsFlightMode = false;
		if (AAshenOathBossCharacter* Boss = Cast<AAshenOathBossCharacter>(ActorInfo->AvatarActor.Get()))
		{
			UCharacterMovementComponent* Movement = Boss->GetCharacterMovement();
			if (Movement->MovementMode == MOVE_Flying)
			{
				if (bWasCancelled && !Boss->IsActorBeingDestroyed())
				{
					Boss->TeleportTo(TakeoffLocation, Boss->GetActorRotation());
				}
				Movement->StopMovementImmediately();
				Movement->SetMovementMode(SavedMovementMode, SavedCustomMovementMode);
			}
		}
	}
	if (bOwnsInvulnerability)
	{
		bOwnsInvulnerability = false;
		if (UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get())
		{
			ASC->RemoveLooseGameplayTag(AshenOathGameplayTags::State_Invulnerable);
		}
	}
	if (IsValid(Star) && !Star->IsActorBeingDestroyed())
	{
		Star->Destroy();
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
